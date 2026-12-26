#include "animation_keys.h"

#include "fields.h"
#include "scalar_math.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace Native
{
    namespace
    {
        // Engine.AnimSequence.AnimationCompressionFormat
        constexpr uint8_t kWhole = 0, kThreeNumbers = 1, kThreeHalves = 2;
        constexpr size_t kRanges = 24; // in front of more than one turn, for the kinds that need them

        // The fourth number from the others, whose squares and its own make 1.
        Quaternion WithFourth(float x, float y, float z)
        {
            const float left = LessMul(z, z, LessMul(y, y, LessMul(x, x, 1.0f)));
            return { x, y, z, left > 0.0f ? std::sqrt(left) : 0.0f };
        }

        // 82387AE8: a little more than 1 / 32768
        constexpr float kHalf = 0x1.0002p-15f;

        Quaternion Mixed(const Quaternion& a, const Quaternion& b, float part)
        {
            const float same_side = MulAdd(b.x, a.x, MulAdd(a.w, b.w, MulAdd(a.y, b.y, a.z * b.z))) >= 0.0f ? 1.0f : -1.0f;
            const float of_a = 1.0f - part, of_b = same_side * part;
            const Quaternion r{ of_a * a.x + b.x * of_b, a.y * of_a + b.y * of_b, a.z * of_a + b.z * of_b, a.w * of_a + b.w * of_b };
            const float squares = MulAdd(r.x, r.x, MulAdd(r.y, r.y, MulAdd(r.w, r.w, r.z * r.z)));
            if (!(squares > 0x1.5798eep-27f))
                return { 0, 0, 0, 1 };
            const float by = float(1.0 / std::sqrt(double(squares)));
            return { r.x * by, r.y * by, r.z * by, r.w * by };
        }
    }

    AnimationKeys::AnimationKeys(ScriptMachine& m, ScriptObject& s)
        : m_length(Field<float>(m, s, u"SequenceLength")), m_frames(Field<int32_t>(m, s, u"NumFrames")), m_turns(Field<uint8_t>(m, s, u"RotationCompressionFormat")), m_uneven(Field<uint8_t>(m, s, u"KeyEncodingFormat") == 1)
    {
        if (Field<uint8_t>(m, s, u"TranslationCompressionFormat") != kWhole || m_turns > kThreeHalves || Field<uint8_t>(m, s, u"KeyEncodingFormat") > 1)
            throw NotWritten("another way of storing animations");
        const ScriptArray &stream = Field<ScriptArray>(m, s, u"CompressedByteStream"), &tracks = Field<ScriptArray>(m, s, u"CompressedTrackOffsets");
        m_keys = { reinterpret_cast<const uint8_t*>(stream.data), size_t(std::max(stream.count, 0)) };
        m_tracks = { reinterpret_cast<const int32_t*>(tracks.data), size_t(std::max(tracks.count, 0)) };
        if (m_tracks.empty())
            throw NotWritten("an animation without stored keys");
    }

    uint32_t AnimationKeys::Half(size_t at) const
    {
        if (at + 2 > m_keys.size())
            throw ScriptError("an animation's key that is not there");
        return uint32_t(m_keys[at]) << 8 | m_keys[at + 1];
    }
    uint32_t AnimationKeys::Word(size_t at) const { return Half(at) << 16 | Half(at + 2); }
    float AnimationKeys::Number(size_t at) const { return std::bit_cast<float>(Word(at)); }

    AnimationKeys::Between AnimationKeys::Find(int32_t keys, size_t times, float seconds, bool loops) const
    {
        const float at = seconds / m_length;
        const int32_t last = keys - 1, after_last = loops ? 0 : last;
        if (keys < 2 || !(at > 0.0f))
            return {};
        if (!(at < 1.0f))
            return { after_last, after_last, 0.0f };
        Between r;
        if (!m_uneven)
        {
            const float key = float(loops ? keys : last) * at, whole = Floor(key);
            r.first = std::min(int32_t(whole), last);
            r.part = key - whole;
            r.second = r.first + 1 > last ? after_last : r.first + 1;
            return r;
        }
        const auto frame_of = [&](int32_t key) { return int32_t(m_frames > 255 ? Half(times + size_t(key) * 2) : Half(times + size_t(key & ~1)) >> (key & 1 ? 0 : 8) & 0xFF); };
        const int32_t count = loops ? m_frames : m_frames - 1;
        const float moment = float(count) * at;
        const int32_t frame = std::max(int32_t(moment) < count - 1 || int32_t(moment) < 0 ? int32_t(moment) : count - 1, 0);
        r.first = std::clamp(int32_t(float(last) * at), 0, last); // a guess, from which it goes on
        if (frame_of(r.first) <= frame)
            while (r.first < last && frame_of(r.first + 1) <= frame)
                r.first++;
        else
            while (r.first > 0 && frame_of(r.first) > frame)
                r.first--;
        r.second = r.first + 1 > last ? after_last : r.first + 1;
        r.part = (moment - float(frame_of(r.first))) / float(std::max(frame_of(r.second) - frame_of(r.first), 1));
        return r;
    }

    Quaternion AnimationKeys::Turn(int32_t track, float seconds, bool loops) const
    {
        const size_t at = size_t(track) * 4 + 2;
        if (at + 1 >= m_tracks.size())
            throw ScriptError("a track that an animation does not have");
        const size_t first = size_t(m_tracks[at]);
        const int32_t keys = m_tracks[at + 1];
        const auto three = [&](size_t from) { return WithFourth(Number(from), Number(from + 4), Number(from + 8)); };
        if (keys == 1)
            return three(first);
        const size_t size = m_turns == kWhole ? 16 : m_turns == kThreeNumbers ? 12 : 6;
        const auto key = [&](int32_t i) -> Quaternion {
            const size_t from = first + kRanges + size_t(i) * size;
            if (m_turns == kWhole)
                return { Number(from), Number(from + 4), Number(from + 8), Number(from + 12) };
            if (m_turns == kThreeNumbers)
                return three(from);
            const auto half = [&](size_t of) { return float(int32_t(Half(of)) - 32767) * kHalf; };
            return WithFourth(half(from), half(from + 2), half(from + 4));
        };
        const Between b = Find(keys, (first + kRanges + size_t(keys) * size + 3) & ~size_t(3), seconds, loops);
        return b.first == b.second ? key(b.first) : Mixed(key(b.first), key(b.second), b.part);
    }

    Vector AnimationKeys::Place(int32_t track, float seconds, bool loops) const
    {
        const size_t at = size_t(track) * 4;
        if (at + 1 >= m_tracks.size())
            throw ScriptError("a track that an animation does not have");
        const size_t first = size_t(m_tracks[at]);
        const int32_t keys = m_tracks[at + 1];
        const auto key = [&](int32_t i) -> Vector { return { Number(first + size_t(i) * 12), Number(first + size_t(i) * 12 + 4), Number(first + size_t(i) * 12 + 8) }; };
        const Between b = Find(keys, (first + size_t(keys) * 12 + 3) & ~size_t(3), seconds, loops);
        const Vector from = key(b.first);
        if (b.first == b.second)
            return from;
        const Vector to = key(b.second);
        return { (to.x - from.x) * b.part + from.x, (to.y - from.y) * b.part + from.y, (to.z - from.z) * b.part + from.z };
    }
}
