#include "wav.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "../vendor/stb_vorbis.h"

namespace wav {
namespace {

uint32_t le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
uint16_t le16(const uint8_t* p) {
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

int16_t clamp16(float v) {
    if (v > 32767.0f) return 32767;
    if (v < -32768.0f) return -32768;
    return static_cast<int16_t>(v);
}

// Interleaved 16-bit frames -> interleaved stereo 48 kHz.
bool convertToStereo48(const int16_t* src, int srcFrames, int channels, int rate, Sample& out) {
    if (srcFrames <= 0 || channels < 1 || rate <= 0) return false;
    const double ratio = static_cast<double>(rate) / static_cast<double>(kSampleRate);
    const size_t dstFrames = static_cast<size_t>(std::ceil(static_cast<double>(srcFrames) / ratio));
    out.pcm.assign(dstFrames * 2, 0);
    out.frames = static_cast<int>(dstFrames);

    auto at = [&](size_t frame, int channel) -> float {
        if (frame >= static_cast<size_t>(srcFrames)) frame = static_cast<size_t>(srcFrames) - 1;
        const int ch = (channels >= 2) ? channel : 0;
        return static_cast<float>(
                   src[frame * static_cast<size_t>(channels) + static_cast<size_t>(ch)]) /
               32768.0f;
    };

    for (size_t i = 0; i < dstFrames; i++) {
        const double srcPos = static_cast<double>(i) * ratio;
        const size_t i0 = static_cast<size_t>(srcPos);
        const float t = static_cast<float>(srcPos - static_cast<double>(i0));
        const float l = at(i0, 0) + (at(i0 + 1, 0) - at(i0, 0)) * t;
        const float r = at(i0, 1) + (at(i0 + 1, 1) - at(i0, 1)) * t;
        out.pcm[i * 2 + 0] = clamp16(l * 32768.0f);
        out.pcm[i * 2 + 1] = clamp16(r * 32768.0f);
    }
    return true;
}

// Converts one source frame to a stereo float pair in [-1, 1].
void frameAt(const uint8_t* data, size_t frameIndex, int channels, int bits, bool isFloat,
             size_t sampleBytes, float& l, float& r) {
    const size_t base = frameIndex * static_cast<size_t>(channels) * sampleBytes;
    float values[2] = {0.0f, 0.0f};
    for (int c = 0; c < channels && c < 2; c++) {
        const uint8_t* p = data + base + static_cast<size_t>(c) * sampleBytes;
        float v = 0.0f;
        if (isFloat && bits == 32) {
            uint32_t raw = le32(p);
            float f;
            std::memcpy(&f, &raw, sizeof f);
            v = f;
        } else if (bits == 16) {
            v = static_cast<float>(static_cast<int16_t>(le16(p))) / 32768.0f;
        } else if (bits == 8) {
            v = (static_cast<float>(p[0]) - 128.0f) / 128.0f;
        } else if (bits == 24) {
            int32_t raw = static_cast<int32_t>(p[0]) | (static_cast<int32_t>(p[1]) << 8) |
                          (static_cast<int32_t>(p[2]) << 16);
            if (raw & 0x800000) raw |= ~0xFFFFFF;  // sign extend
            v = static_cast<float>(raw) / 8388608.0f;
        } else if (bits == 32) {
            v = static_cast<float>(static_cast<int32_t>(le32(p))) / 2147483648.0f;
        }
        values[c] = v;
    }
    l = values[0];
    r = (channels >= 2) ? values[1] : values[0];
}

bool decodeOgg(const std::string& path, Sample& out, std::string& error) {
    int err = 0;
    stb_vorbis* v = stb_vorbis_open_filename(path.c_str(), &err, nullptr);
    if (!v) {
        error = "not an ogg vorbis file (error " + std::to_string(err) + ")";
        return false;
    }
    const stb_vorbis_info info = stb_vorbis_get_info(v);
    const int channels = info.channels;
    if (channels < 1) {
        stb_vorbis_close(v);
        error = "ogg has no channels";
        return false;
    }
    const int rate = static_cast<int>(info.sample_rate);

    // Pull the whole stream: BMS keysounds are short, and the mixer wants a
    // stable buffer it can point voices at.
    constexpr int kChunk = 4096;
    std::vector<int16_t> all;
    std::vector<int16_t> tmp(static_cast<size_t>(kChunk) * static_cast<size_t>(channels));
    for (;;) {
        // The last argument is frames *per channel*, not the length of the buffer:
        // passing the buffer size made stb_vorbis write channels times further than
        // the vector, which corrupted the heap and swallowed whole keysounds.
        const int got =
            stb_vorbis_get_samples_short_interleaved(v, channels, tmp.data(), kChunk);
        if (got <= 0) break;
        all.insert(all.end(), tmp.begin(),
                   tmp.begin() + static_cast<size_t>(got) * static_cast<size_t>(channels));
    }
    stb_vorbis_close(v);

    const int frames = static_cast<int>(all.size() / static_cast<size_t>(std::max(channels, 1)));
    if (frames <= 0) {
        error = "ogg decoded to nothing";
        return false;
    }
    return convertToStereo48(all.data(), frames, channels, rate, out);
}

}  // namespace

bool decode(const uint8_t* data, size_t size, Sample& out, std::string& error) {
    out = Sample{};
    if (size < 12 || std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WAVE", 4) != 0) {
        error = "not a RIFF/WAVE file";
        return false;
    }
    int channels = 0;
    int bits = 0;
    int rate = 0;
    bool isFloat = false;
    const uint8_t* pcm = nullptr;
    size_t pcmSize = 0;

    size_t pos = 12;
    while (pos + 8 <= size) {
        const uint8_t* id = data + pos;
        const uint32_t chunkSize = le32(data + pos + 4);
        const size_t body = pos + 8;
        if (body > size) break;
        if (std::memcmp(id, "fmt ", 4) == 0 && chunkSize >= 16 && body + 16 <= size) {
            const uint16_t format = le16(data + body);
            channels = le16(data + body + 2);
            rate = static_cast<int>(le32(data + body + 4));
            bits = le16(data + body + 14);
            isFloat =
                (format == 3) || (format == 0xFFFE && chunkSize >= 18 && le16(data + body + 24) == 3);
        } else if (std::memcmp(id, "data", 4) == 0) {
            pcm = data + body;
            pcmSize = chunkSize;
            if (body + pcmSize > size) pcmSize = size - body;
        }
        pos = body + chunkSize + (chunkSize & 1);
    }

    if (!pcm || channels < 1 || channels > 2 || bits == 0 || rate <= 0) {
        error = "unsupported WAV layout";
        return false;
    }
    const size_t sampleBytes = static_cast<size_t>(bits) / 8;
    const size_t frameBytes = sampleBytes * static_cast<size_t>(channels);
    if (frameBytes == 0) {
        error = "bad frame size";
        return false;
    }
    const size_t srcFrames = pcmSize / frameBytes;
    if (srcFrames == 0) {
        error = "empty data chunk";
        return false;
    }

    // Normalise to interleaved s16 first, then share the resampler with ogg.
    std::vector<int16_t> interleaved(srcFrames * 2);
    for (size_t i = 0; i < srcFrames; i++) {
        float l = 0.0f, r = 0.0f;
        frameAt(pcm, i, channels, bits, isFloat, sampleBytes, l, r);
        interleaved[i * 2 + 0] = clamp16(l * 32768.0f);
        interleaved[i * 2 + 1] = clamp16(r * 32768.0f);
    }
    return convertToStereo48(interleaved.data(), static_cast<int>(srcFrames), 2, rate, out);
}

bool load(const std::string& path, Sample& out, std::string& error) {
    std::string lowered;
    for (char c : path) lowered += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const bool looksOgg = lowered.size() > 4 && lowered.compare(lowered.size() - 4, 4, ".ogg") == 0;
    if (looksOgg) return decodeOgg(path, out, error);

    // One fread of the whole file instead of an istreambuf_iterator walk, which
    // is called once per keysound and adds up quickly on a chart with hundreds.
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) {
        error = "cannot open " + path;
        return false;
    }
    std::vector<uint8_t> bytes;
    if (std::fseek(file, 0, SEEK_END) == 0) {
        const long size = std::ftell(file);
        std::rewind(file);
        if (size > 0) {
            bytes.resize(static_cast<size_t>(size));
            const size_t got = std::fread(bytes.data(), 1, bytes.size(), file);
            bytes.resize(got);
        }
    }
    std::fclose(file);
    if (bytes.empty()) {
        error = "empty file " + path;
        return false;
    }
    if (decode(bytes.data(), bytes.size(), out, error)) return true;
    // Unknown extension or a non-RIFF payload: give the ogg decoder a turn.
    std::string oggError;
    if (decodeOgg(path, out, oggError)) return true;
    error += "; " + oggError;
    return false;
}

}  // namespace wav
