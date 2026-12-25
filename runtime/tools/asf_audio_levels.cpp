// asf_audio_levels: decodes the audio stream of an ASF file (.wma, or a .wmv's audio) with the
// runtime's own WMA / WMA Pro decoder (audio/wma_stream.h) and prints its level every 250 ms
// (RMS and peak, dBFS), to see where a movie's sound ends. Read-only; prints numbers only.
//   AsfAudioLevels FILE [STEP_MS]

#include "asf_reader.h"
#include "wma_stream.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: AsfAudioLevels FILE [STEP_MS]\n");
        return 2;
    }
    const int step_ms = argc > 2 ? std::atoi(argv[2]) : 250;
    std::ifstream in(argv[1], std::ios::binary);
    const std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    Audio::AsfAudioStream stream;
    std::string error;
    if (!Audio::ReadAsfAudio(file, stream, error))
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    Audio::WmaStreamDecoder decoder;
    if (!decoder.Open(std::move(stream), error))
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::vector<float> samples;
    while (decoder.DecodeNext(samples))
    {
    }
    const uint32_t channels = decoder.Channels(), rate = decoder.SampleRate();
    const size_t frames = channels ? samples.size() / channels : 0;
    std::printf("%u Hz, %u channels, %zu frames = %.3f s\n", rate, channels, frames, double(frames) / rate);
    const size_t step = size_t(rate) * step_ms / 1000;
    for (size_t start = 0; step > 0 && start < frames; start += step)
    {
        double sum = 0, peak = 0;
        const size_t end = std::min(frames, start + step);
        for (size_t i = start * channels; i < end * channels; i++)
        {
            sum += double(samples[i]) * samples[i];
            peak = std::max(peak, double(std::fabs(samples[i])));
        }
        const double rms = std::sqrt(sum / double((end - start) * channels));
        std::printf("%7.3f s  rms %6.1f dBFS  peak %6.1f dBFS\n", double(start) / rate, rms > 0 ? 20 * std::log10(rms) : -999.0,
                    peak > 0 ? 20 * std::log10(peak) : -999.0);
    }
    return 0;
}
