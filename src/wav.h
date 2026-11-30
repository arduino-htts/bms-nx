// Minimal WAV reader that produces the one format the mixer wants:
// interleaved stereo, 48 kHz, signed 16-bit.
//
// Supports PCM 8/16/24/32 and IEEE float 32, mono or stereo, any sample rate
// (linear resampling). No SDL dependency, so it is unit tested on a PC.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace wav {

constexpr int kSampleRate = 48000;

struct Sample {
    std::vector<int16_t> pcm;  // interleaved stereo
    int frames = 0;            // pcm.size() / 2
    double seconds() const { return static_cast<double>(frames) / kSampleRate; }
};

// Returns false and fills `error` when the file is missing or not a WAV we can
// read. `pcm` is left empty in that case.
bool load(const std::string& path, Sample& out, std::string& error);

// Decodes from memory; used by tests and by load().
bool decode(const uint8_t* data, size_t size, Sample& out, std::string& error);

}  // namespace wav
