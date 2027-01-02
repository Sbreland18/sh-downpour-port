// asf_reader.h on small ASF files built here: a single-payload packet, an object split over
// two packets, a multiple-payload packet, and audio spread undone; a film with both streams, read from a file bit by bit.
#include "asf_reader.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace
{
    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        if (!ok)
        {
            std::printf("FAIL: %s\n", what);
            g_failures++;
        }
    }

    struct Writer
    {
        std::vector<uint8_t> b;
        void U8(uint32_t v) { b.push_back(uint8_t(v)); }
        void U16(uint32_t v) { U8(v), U8(v >> 8); }
        void U32(uint32_t v) { U16(v), U16(v >> 16); }
        void U64(uint64_t v) { U32(uint32_t(v)), U32(uint32_t(v >> 32)); }
        void Bytes(const uint8_t* p, size_t n) { b.insert(b.end(), p, p + n); }
        void Zero(size_t n) { b.insert(b.end(), n, 0); }
        void At32(size_t at, uint32_t v) { for (int i = 0; i < 4; i++) b[at + i] = uint8_t(v >> (8 * i)); }
        void At64(size_t at, uint64_t v) { for (int i = 0; i < 8; i++) b[at + i] = uint8_t(v >> (8 * i)); }
    };

    const uint8_t kHeader[16] = {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
    const uint8_t kData[16] = {0x36, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
    const uint8_t kFileProps[16] = {0xA1, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11, 0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65};
    const uint8_t kStreamProps[16] = {0x91, 0x07, 0xDC, 0xB7, 0xB7, 0xA9, 0xCF, 0x11, 0x8E, 0xE6, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65};
    const uint8_t kAudio[16] = {0x40, 0x9E, 0x69, 0xF8, 0x4D, 0x5B, 0xCF, 0x11, 0xA8, 0xFD, 0x00, 0x80, 0x5F, 0x5C, 0x44, 0x2B};
    const uint8_t kVideo[16] = {0xC0, 0xEF, 0x19, 0xBC, 0x4D, 0x5B, 0xCF, 0x11, 0xA8, 0xFD, 0x00, 0x80, 0x5F, 0x5C, 0x44, 0x2B};
    const uint8_t kSpread[16] = {0x50, 0xCD, 0xC3, 0xBF, 0x8F, 0x61, 0xCF, 0x11, 0x8B, 0xB2, 0x00, 0xAA, 0x00, 0xB4, 0xE2, 0x20};
    const uint8_t kNoEc[16] = {};
    constexpr uint32_t kPacket = 64;

    // Header (file properties + one audio stream) and the data object's start.
    Writer Begin(bool spread)
    {
        Writer w;
        w.Bytes(kHeader, 16), w.U64(0), w.U32(2), w.U8(1), w.U8(2);
        w.Bytes(kFileProps, 16), w.U64(104), w.Zero(16 + 8 * 6), w.U32(0), w.U32(kPacket), w.U32(kPacket), w.U32(0);
        const uint32_t ec_len = spread ? 8 : 0;
        w.Bytes(kStreamProps, 16), w.U64(78 + 22 + ec_len), w.Bytes(kAudio, 16), w.Bytes(spread ? kSpread : kNoEc, 16);
        w.U64(0), w.U32(22), w.U32(ec_len), w.U16(1), w.U32(0);
        w.U16(0x0161), w.U16(2), w.U32(44100), w.U32(16000), w.U16(8), w.U16(16), w.U16(4), w.U32(0x11223344);
        if (spread)
            w.U8(2), w.U16(8), w.U16(4), w.U16(1), w.U8(0); // span 2, packet 8, chunk 4, silence 1 byte
        w.At64(16, w.b.size());
        w.Bytes(kData, 16), w.U64(0), w.Zero(16), w.U64(0), w.U16(0x0101);
        return w;
    }

    // One packet holding one payload: stream 1, object `number`, `offset`, of an object of
    // `size` bytes. Length type flags 0x08 (padding length in a byte), properties 0x5D (byte
    // object number, dword offset, byte replicated length).
    void SinglePayload(Writer& w, uint32_t number, uint32_t offset, uint32_t size, const uint8_t* data, uint32_t n)
    {
        const size_t start = w.b.size();
        const uint32_t used = 1 + 1 + 1 + 4 + 2 + 1 + 1 + 4 + 1 + 8 + n;
        w.U8(0x08), w.U8(0x5D), w.U8(kPacket - used), w.U32(0), w.U16(0);
        w.U8(0x81), w.U8(number), w.U32(offset), w.U8(8), w.U32(size), w.U32(0);
        w.Bytes(data, n);
        w.Zero(kPacket - (w.b.size() - start));
    }

    std::vector<uint8_t> Finish(Writer& w) { return w.b; }

    // Pictures in stream 2, and if it is wanted sound in stream 1. The times in the file begin at 3000.
    constexpr uint32_t kFilmPacket = 80;
    Writer BeginFilm(bool sound, uint32_t packet = kFilmPacket)
    {
        Writer w;
        w.Bytes(kHeader, 16), w.U64(0), w.U32(2), w.U8(1), w.U8(2);
        w.Bytes(kFileProps, 16), w.U64(104), w.Zero(16 + 8 * 5), w.U64(3000), w.U32(0), w.U32(packet), w.U32(packet), w.U32(0);
        if (sound)
        {
            w.Bytes(kStreamProps, 16), w.U64(78 + 18), w.Bytes(kAudio, 16), w.Bytes(kNoEc, 16);
            w.U64(0), w.U32(18), w.U32(0), w.U16(1), w.U32(0);
            w.U16(0x0161), w.U16(2), w.U32(44100), w.U32(16000), w.U16(8), w.U16(16), w.U16(0);
        }
        w.Bytes(kStreamProps, 16), w.U64(78 + 11 + 45), w.Bytes(kVideo, 16), w.Bytes(kNoEc, 16);
        w.U64(0), w.U32(11 + 45), w.U32(0), w.U16(2), w.U32(0);
        w.U32(320), w.U32(240), w.U8(2), w.U16(45);
        w.U32(45), w.U32(320), w.U32(240), w.U16(1), w.U16(24), w.U32(0x33564D57), w.Zero(20), w.Bytes(reinterpret_cast<const uint8_t*>("codec"), 5);
        w.At64(16, w.b.size());
        w.Bytes(kData, 16), w.U64(0), w.Zero(16), w.U64(0), w.U16(0x0101);
        return w;
    }
    // A packet with a part of a picture, of a sound, and two small pictures in one payload
    void FilmPacket(Writer& w, const uint8_t* data, uint32_t number, uint32_t offset)
    {
        const size_t start = w.b.size();
        w.U8(0x09), w.U8(0x5D), w.U8(0), w.U32(0), w.U16(0), w.U8(0x83);
        w.U8(0x82), w.U8(number), w.U32(offset), w.U8(8), w.U32(8), w.U32(3040), w.U16(4), w.Bytes(data + offset, 4);
        w.U8(0x01), w.U8(number), w.U32(0), w.U8(8), w.U32(2), w.U32(2000), w.U16(2), w.Bytes(data, 2);
        w.U8(0x01), w.U8(number + 1), w.U32(3100), w.U8(1), w.U8(20), w.U16(5), w.U8(1), w.U8(7), w.U8(2), w.U8(8), w.U8(9);
        w.b[start + 2] = uint8_t(kFilmPacket - (w.b.size() - start));
        w.Zero(kFilmPacket - (w.b.size() - start));
    }
}

int main()
{
    using namespace Audio;
    const uint8_t a[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    std::string error;
    {
        // Object 0 whole in one packet; object 1 split over two packets.
        Writer w = Begin(false);
        SinglePayload(w, 0, 0, 8, a, 8);
        SinglePayload(w, 1, 0, 16, a, 10);
        SinglePayload(w, 1, 10, 16, a + 10, 6);
        // Multiple payloads (flags 0x09, payload length type word): objects 2 and 3.
        const size_t start = w.b.size();
        w.U8(0x09), w.U8(0x5D), w.U8(0), w.U32(0), w.U16(0), w.U8(0x82);
        for (uint32_t k = 0; k < 2; k++)
            w.U8(0x01), w.U8(2 + k), w.U32(0), w.U8(8), w.U32(4), w.U32(0), w.U16(4), w.Bytes(a + 4 * k, 4);
        w.b[start + 2] = uint8_t(kPacket - (w.b.size() - start));
        w.Zero(kPacket - (w.b.size() - start));
        AsfAudioStream s;
        const bool ok = ReadAsfAudio(Finish(w), s, error);
        Expect(ok, error.c_str());
        Expect(s.format_tag == 0x0161 && s.channels == 2 && s.sample_rate == 44100 && s.block_align == 8, "stream properties");
        Expect(s.extradata.size() == 4 && s.extradata[0] == 0x44, "extradata");
        Expect(s.objects.size() == 4, "four media objects");
        if (s.objects.size() == 4)
        {
            Expect(s.objects[0].size() == 8 && std::memcmp(s.objects[0].data(), a, 8) == 0, "object 0");
            Expect(s.objects[1].size() == 16 && std::memcmp(s.objects[1].data(), a, 16) == 0, "object 1 put back together");
            Expect(s.objects[2].size() == 4 && s.objects[2][0] == 1 && s.objects[3][0] == 5, "multiple payloads");
        }
    }
    {
        // Audio spread: span 2, 8-byte packets, 4-byte chunks. Row order 0 1 | 2 3 | written as
        // columns: chunk n of the output comes from row + col * 2.
        Writer w = Begin(true);
        const uint8_t written[16] = {0, 0, 0, 0, 2, 2, 2, 2, 1, 1, 1, 1, 3, 3, 3, 3};
        SinglePayload(w, 0, 0, 16, written, 16);
        AsfAudioStream s;
        const bool ok = ReadAsfAudio(Finish(w), s, error);
        Expect(ok && s.objects.size() == 1, "spread object");
        if (ok && s.objects.size() == 1)
            Expect(s.objects[0][0] == 0 && s.objects[0][4] == 1 && s.objects[0][8] == 2 && s.objects[0][12] == 3, "spread undone");
    }
    {
        AsfAudioStream s;
        Expect(!ReadAsfAudio(std::vector<uint8_t>(64, 0), s, error), "not ASF is refused");
    }
    {
        const std::filesystem::path path = std::filesystem::temp_directory_path() / "downpour_asf_reader_test.wmv";
        const auto write = [&](const std::vector<uint8_t>& bytes) { std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size())); };
        Writer w = BeginFilm(true);
        FilmPacket(w, a, 5, 0), FilmPacket(w, a, 5, 4);
        write(w.b);
        {
            AsfFile file;
            const bool ok = file.Open(path, error);
            Expect(ok, error.c_str());
            Expect(ok && file.Video() && file.Video()->codec == 0x33564D57 && file.Video()->width == 320 && file.Video()->height == 240, "a film's pictures");
            Expect(ok && file.Video()->extradata == std::vector<uint8_t>{'c', 'o', 'd', 'e', 'c'} && file.Audio() && file.Audio()->sample_rate == 44100, "what their decoder needs, and the sound beside them");
            std::vector<AsfObject> all;
            for (AsfObject one; ok && file.Next(one);)
                all.push_back(one);
            Expect(all.size() == 7, "all objects of both packets");
            if (all.size() == 7)
            {
                Expect(all[0].stream == 1 && all[0].time == 0 && all[0].data.size() == 2 && !all[0].key, "one before the beginning counts as there");
                Expect(all[1].time == 100 && all[1].data == std::vector<uint8_t>{7} && all[2].time == 120 && all[2].data == std::vector<uint8_t>{8, 9}, "small ones together in one payload");
                Expect(all[3].stream == 2 && all[3].key && all[3].time == 40 && all[3].data == std::vector<uint8_t>(a, a + 8), "a picture out of two packets");
            }
            AsfObject none;
            Expect(!file.Next(none), "the end stays the end");
        }
        w.b.resize(w.b.size() - 1), write(w.b);
        {
            AsfFile file;
            int count = 0;
            for (AsfObject one; (count || file.Open(path, error)) && file.Next(one);)
                count++;
            Expect(count == 4, "a packet that is cut off is left out, but not the half of a picture before it");
            AsfAudioStream s;
            Writer silent = BeginFilm(false);
            Expect(!ReadAsfAudio(silent.b, s, error) && error == "no audio stream", "a film without sound");
            silent.b.resize(40), write(silent.b);
            Expect(!file.Open(path, error) && error == "the file ends in its header", "a file that ends in its header");
            write({1, 2, 3});
            Expect(!file.Open(path, error) && error == "the file cannot be read", "one that is too short");
            write(std::vector<uint8_t>(40, 1));
            Expect(!file.Open(path, error) && error == "not an ASF file", "one of another kind");
            write(BeginFilm(true, 1u << 30).b);
            Expect(!file.Open(path, error), "packets that are too large");
        }
        std::filesystem::remove(path);
    }
    std::printf("%s\n", g_failures == 0 ? "asf_reader: all passed" : "asf_reader: FAILED");
    return g_failures == 0 ? 0 : 1;
}
