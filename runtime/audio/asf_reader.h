#pragma once
// A minimal reader for ASF files (.wma, .wmv), written from Microsoft's
// published ASF specification (revision 01.20.05): the header's File Properties and Stream
// Properties objects, then the Data object's fixed-size packets, whose payloads are put back
// together into media objects. Only what playing one from its start needs: the first audio and the
// first video stream, no index, no seeking.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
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

    struct AsfVideoStream
    {
        uint8_t stream_number = 0;
        uint32_t codec = 0; // four letters, the first lowest: "WMV3"
        uint32_t width = 0, height = 0;
        std::vector<uint8_t> extradata;
    };

    struct AsfObject // a picture, or some blocks of sound
    {
        uint8_t stream = 0;
        bool key = false;  // a picture that needs none before it
        uint32_t time = 0; // when it is shown, in milliseconds
        std::vector<uint8_t> data;
    };

    class AsfParser
    {
    public:
        struct Spread
        {
            uint32_t span = 1, packet = 0, chunk = 0;
        };
        static constexpr uint64_t kDataStart = 50; // bytes of the data object in front of the packets
        static constexpr uint64_t kLargestHeader = 1 << 26;
        static constexpr uint32_t kLargestObject = 1 << 24; // that memory is set aside for

        // How much ReadHeader wants, which is where the packets begin; `start` is the file's first 30 bytes. 0: not ASF
        static uint64_t HeaderSize(const uint8_t* start);
        bool ReadHeader(const uint8_t* data, size_t size, std::string& error);
        void ReadPacket(const uint8_t* packet, std::vector<AsfObject>& out); // PacketSize() bytes; what is complete then goes to `out`
        void Finish(std::vector<AsfObject>& out);                            // after the last packet

        const AsfAudioStream* Audio() const { return m_has_audio ? &m_audio : nullptr; } // without its objects
        const AsfVideoStream* Video() const { return m_has_video ? &m_video : nullptr; }
        uint32_t PacketSize() const { return m_packet_size; }
        uint64_t DataSize() const { return m_data_size; } // of all packets

    private:
        struct Assembly // an object that comes in several payloads
        {
            AsfObject object;
            uint32_t size = 0;
            bool goes_on = false;
        };
        void Done(Assembly& one, uint8_t stream, std::vector<AsfObject>& out);

        AsfAudioStream m_audio;
        AsfVideoStream m_video;
        bool m_has_audio = false, m_has_video = false;
        uint32_t m_packet_size = 0, m_preroll = 0;
        uint64_t m_data_size = 0;
        Spread m_spread;
        std::map<uint8_t, Assembly> m_open;
    };

    // Reads a file bit by bit.
    class AsfFile
    {
    public:
        bool Open(const std::filesystem::path& path, std::string& error);
        const AsfAudioStream* Audio() const { return m_parser.Audio(); }
        const AsfVideoStream* Video() const { return m_parser.Video(); }
        bool Next(AsfObject& out); // false at the end

    private:
        std::ifstream m_file;
        AsfParser m_parser;
        std::vector<uint8_t> m_packet;
        std::vector<AsfObject> m_ready;
        size_t m_next = 0;
        uint64_t m_left = 0;
        bool m_ended = false;
    };
}
