#pragma once
// A minimal reader for the audio stream of an ASF file (.wma), written from Microsoft's
// published ASF specification (revision 01.20.05): the header's File Properties and Stream
// Properties objects, then the Data object's fixed-size packets, whose payloads are put back
// together into media objects. Only what the dashboard music player needs (Pocketbike Racer's
// WMA soundtrack, see kernel/xmp_music.h): one audio stream, no index, no seeking.

#include <cstdint>
#include <string>
#include <vector>

namespace Audio
{
    struct AsfAudioStream
    {
        // WAVEFORMATEX of the stream (0x0161 WMA, 0x0162 WMA Pro, 0x0163 WMA Lossless).
        uint16_t format_tag = 0;
        uint16_t channels = 0;
        uint32_t sample_rate = 0;
        uint32_t bytes_per_second = 0;
        uint16_t block_align = 0;
        uint16_t bits_per_sample = 0;
        std::vector<uint8_t> extradata; // the codec's data after the WAVEFORMATEX (cbSize bytes)
        uint8_t stream_number = 0;
        // The stream's media objects in order (audio spread already undone), each a whole
        // number of blocks of block_align bytes for the WMA codecs.
        std::vector<std::vector<uint8_t>> objects;
    };

    // Parses `file` (a whole .wma). False with `error` set if it is not an ASF file with an
    // audio stream this reader understands.
    bool ReadAsfAudio(const std::vector<uint8_t>& file, AsfAudioStream& out, std::string& error);
}
