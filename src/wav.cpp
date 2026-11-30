#include "wav.h"

#include <cmath>
#include <cstring>
#include <fstream>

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
            isFloat = (format == 3) || (format == 0xFFFE && chunkSize >= 18 && le16(data + body + 24) == 3);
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

    const double ratio = static_cast<double>(rate) / static_cast<double>(kSampleRate);
    const size_t dstFrames = static_cast<size_t>(std::ceil(static_cast<double>(srcFrames) / ratio));
    out.pcm.resize(dstFrames * 2);
    out.frames = static_cast<int>(dstFrames);

    for (size_t i = 0; i < dstFrames; i++) {
        const double srcPos = static_cast<double>(i) * ratio;
        const size_t i0 = static_cast<size_t>(srcPos);
        const size_t i1 = (i0 + 1 < srcFrames) ? i0 + 1 : i0;
        const float t = static_cast<float>(srcPos - static_cast<double>(i0));
        float l0, r0, l1, r1;
        frameAt(pcm, i0, channels, bits, isFloat, sampleBytes, l0, r0);
        frameAt(pcm, i1, channels, bits, isFloat, sampleBytes, l1, r1);
        const float l = l0 + (l1 - l0) * t;
        const float r = r0 + (r1 - r0) * t;
        out.pcm[i * 2 + 0] = clamp16(l * 32768.0f);
        out.pcm[i * 2 + 1] = clamp16(r * 32768.0f);
    }
    return true;
}

bool load(const std::string& path, Sample& out, std::string& error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        error = "cannot open " + path;
        return false;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return decode(bytes.data(), bytes.size(), out, error);
}

}  // namespace wav
