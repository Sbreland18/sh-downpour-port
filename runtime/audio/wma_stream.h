#pragma once
// Decodes the audio stream of a .wma file (asf_reader.h) with FFmpeg's WMA (wmav2) or WMA Pro
// decoder, one block_align packet at a time, to interleaved float samples at the file's rate.

#include "asf_reader.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Audio
{
    class WmaStreamDecoder
    {
    public:
        WmaStreamDecoder();
        ~WmaStreamDecoder();
        WmaStreamDecoder(const WmaStreamDecoder&) = delete;
        WmaStreamDecoder& operator=(const WmaStreamDecoder&) = delete;

        // Takes the parsed stream. False with `error` if its codec is not WMA or WMA Pro, or
        // FFmpeg would not open it.
        bool Open(AsfAudioStream stream, std::string& error);
        uint32_t SampleRate() const;
        uint32_t Channels() const;
        // Appends the next packet's samples (interleaved, Channels() per frame) to `out`.
        // False at the end of the stream. A packet FFmpeg rejects is skipped (logged once).
        bool DecodeNext(std::vector<float>& out);
        // For a stream that is read while it plays: opened without objects, it gets one after the
        // other, and DecodeNext is false whenever it needs the next one.
        void Add(std::vector<uint8_t> object);

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
