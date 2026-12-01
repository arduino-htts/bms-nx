#include "audio.h"

#include <SDL2/SDL.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace audio {
namespace {

constexpr int kMaxVoices = 128;

struct Voice {
    const wav::Sample* sample = nullptr;
    size_t pos = 0;  // in frames
    float gain = 1.0f;
    bool active = false;
    bool background = false;  // long BGM sample: must not be stolen by a drum hit
    int tag = -1;             // #WAV id, so a retrigger can cut the previous one
};

SDL_AudioDeviceID g_device = 0;
std::mutex g_mutex;
Voice g_voices[kMaxVoices];
// Per-callback mixing buffer in float, sized when the device opens.
std::vector<float> g_accum;
std::atomic<unsigned long> g_triggerCount{0};
std::atomic<uint64_t> g_framesPlayed{0};
std::atomic<float> g_master{0.7f};
std::atomic<int> g_active{0};
std::atomic<int> g_dropped{0};
int16_t g_mixBuffer[8192 * 2];

void startLocked(const wav::Sample* sample, float gain, bool background, int tag) {
    if (!sample || sample->frames <= 0) return;

    // Retriggering the same key sound (#WAV id) cuts its previous instance, which
    // is what players expect from a long key sound: mashing one key must not
    // stack it. BGM passes -1 and is therefore left alone.
    if (tag >= 0) {
        for (int i = 0; i < kMaxVoices; i++) {
            Voice& v = g_voices[i];
            if (v.active && v.tag == tag) {
                v.sample = sample;
                v.pos = 0;
                v.gain = gain;
                v.background = background;
                return;
            }
        }
    }

    for (int i = 0; i < kMaxVoices; i++) {
        if (!g_voices[i].active) {
            g_voices[i] = Voice{sample, 0, gain, true, background, tag};
            return;
        }
    }
    // Steal by *completion ratio*, not by absolute position. A long BGM sample
    // sits at a large position for minutes, so picking "largest pos" threw the
    // music away whenever a drum hit needed a voice: the track broke into
    // fragments and only the sparse keysounds survived. Prefer, in order:
    //   a nearly finished new note > a nearly finished BGM > anything.
    int bestNote = -1, bestAny = -1;
    float bestNoteRatio = -1.0f, bestAnyRatio = -1.0f;
    for (int i = 0; i < kMaxVoices; i++) {
        const Voice& v = g_voices[i];
        if (!v.active || !v.sample || v.sample->frames <= 0) continue;
        const float ratio = static_cast<float>(v.pos) / static_cast<float>(v.sample->frames);
        if (!v.background && ratio > bestNoteRatio) {
            bestNoteRatio = ratio;
            bestNote = i;
        }
        if (ratio > bestAnyRatio) {
            bestAnyRatio = ratio;
            bestAny = i;
        }
    }
    const int steal = (bestNote >= 0) ? bestNote : bestAny;
    if (steal < 0) return;
    g_voices[steal] = Voice{sample, 0, gain, true, background, tag};
    g_dropped.fetch_add(1, std::memory_order_relaxed);
}

void callback(void* /*userdata*/, Uint8* stream, int len) {
    const int frames = len / 4;  // stereo s16
    if (frames <= 0) return;
    std::memset(stream, 0, static_cast<size_t>(len));
    int16_t* out = reinterpret_cast<int16_t*>(stream);
    const float master = g_master.load(std::memory_order_relaxed);
    int active = 0;

    std::lock_guard<std::mutex> lock(g_mutex);
    for (Voice& v : g_voices) {
        if (!v.active || !v.sample) continue;
        const int16_t* src = v.sample->pcm.data();
        const int total = v.sample->frames;
        int produced = 0;
        while (produced < frames && v.pos < static_cast<size_t>(total)) {
            // Keysounds are mastered hot; summing many at unity clips hard and
            // turns into distortion, which reads as "noisy" rather than loud.
            const float g = v.gain * master * 0.45f;
            const int32_t l = src[v.pos * 2 + 0];
            const int32_t r = src[v.pos * 2 + 1];
            int32_t mixed = out[produced * 2 + 0] + static_cast<int32_t>(l * g);
            out[produced * 2 + 0] = static_cast<int16_t>(mixed > 32767 ? 32767 : (mixed < -32768 ? -32768 : mixed));
            mixed = out[produced * 2 + 1] + static_cast<int32_t>(r * g);
            out[produced * 2 + 1] = static_cast<int16_t>(mixed > 32767 ? 32767 : (mixed < -32768 ? -32768 : mixed));
            v.pos++;
            produced++;
        }
        if (v.pos >= static_cast<size_t>(total)) v.active = false;
        else active++;
    }

    g_framesPlayed.fetch_add(static_cast<uint64_t>(frames), std::memory_order_relaxed);
    g_active.store(active, std::memory_order_relaxed);
}

}  // namespace

bool init() {
    if (g_device != 0) return true;
    SDL_AudioSpec want{};
    want.freq = wav::kSampleRate;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    // 1024 frames is about 21 ms at 48 kHz. 512 was tried for tighter timing but
    // the console underruns at that size and the result is crackling, which is
    // worse than the delay it saved.
    want.samples = 1024;
    want.callback = callback;
    want.userdata = nullptr;

    SDL_AudioSpec have{};
    g_device = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (g_device == 0) {
        std::printf("audio: SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        return false;
    }
    std::printf("audio: %d Hz, %d channels, %d samples/buffer\n", have.freq, have.channels,
                have.samples);
    g_accum.assign(static_cast<size_t>(have.samples > 0 ? have.samples : want.samples) * 2, 0.0f);
    SDL_PauseAudioDevice(g_device, 0);
    return true;
}

void shutdown() {
    if (g_device != 0) {
        SDL_CloseAudioDevice(g_device);
        g_device = 0;
    }
    stopAll();
}

double positionMs() {
    const uint64_t frames = g_framesPlayed.load(std::memory_order_relaxed);
    return static_cast<double>(frames) * 1000.0 / static_cast<double>(wav::kSampleRate);
}

void trigger(const wav::Sample* sample, float gain, bool background, int tag) {
    if (g_device == 0) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    startLocked(sample, gain, background, tag);
    g_triggerCount.fetch_add(1, std::memory_order_relaxed);
}

unsigned long triggerCount() { return g_triggerCount.load(std::memory_order_relaxed); }

int activeVoices() { return g_active.load(std::memory_order_relaxed); }

void setMasterVolume(float v) {
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    g_master.store(v, std::memory_order_relaxed);
}

void stopAll() {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (Voice& v : g_voices) v.active = false;
    g_active.store(0, std::memory_order_relaxed);
}

int droppedTriggers() { return g_dropped.load(std::memory_order_relaxed); }

}  // namespace audio
