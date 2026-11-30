// Host-side trigger simulation: which keysounds does this chart actually fire,
// how long is each one, and what does the first N seconds of the mix look like.
//
//   ./inspect <chart> --triggers
//   ./inspect <chart> --render out.wav      (mixes the chart offline)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../src/bms.h"
#include "../src/wav.h"

namespace {

struct Loaded {
    std::vector<wav::Sample> samples;  // by id
    std::vector<int> triggers;         // by id
    std::string firstError;
};

void loadAll(const bms::Chart& chart, Loaded& out) {
    const size_t n = chart.wavPaths.size();
    out.samples.resize(n);
    out.triggers.assign(n, 0);
    for (size_t id = 1; id < n; id++) {
        if (chart.wavPaths[id].empty()) continue;
        const std::string path = bms::resolveKeysound(chart, chart.wavPaths[id]);
        if (path.empty()) continue;
        std::string err;
        if (!wav::load(path, out.samples[id], err) && out.firstError.empty()) out.firstError = err;
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: %s <chart.bms> --triggers|--render <out.wav>\n", argv[0]);
        return 2;
    }
    bms::Chart chart;
    std::string err;
    if (!bms::parseFile(argv[1], chart, err)) {
        std::printf("parse failed: %s\n", err.c_str());
        return 1;
    }
    Loaded loaded;
    loadAll(chart, loaded);

    const std::string mode = argv[2];

    if (mode == "--triggers") {
        for (const bms::Note& n : chart.notes)
            if (n.wav > 0 && static_cast<size_t>(n.wav) < loaded.triggers.size())
                loaded.triggers[static_cast<size_t>(n.wav)]++;

        // Longest samples first: are the long background files actually used?
        std::vector<size_t> order;
        for (size_t id = 1; id < loaded.samples.size(); id++)
            if (!chart.wavPaths[id].empty()) order.push_back(id);
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return loaded.samples[a].seconds() > loaded.samples[b].seconds();
        });

        std::printf("%-24s %8s %8s %8s\n", "declared", "seconds", "frames", "triggers");
        for (size_t id : order) {
            std::printf("%-24s %8.2f %8d %8d%s\n", chart.wavPaths[id].c_str(),
                        loaded.samples[id].seconds(), loaded.samples[id].frames,
                        loaded.triggers[id], loaded.triggers[id] == 0 ? "   <-- never fired" : "");
        }
        long total = 0;
        for (int t : loaded.triggers) total += t;
        std::printf("\ntotal triggers: %ld over %d keysounds\n", total,
                    static_cast<int>(loaded.samples.size() - 1));
        if (!loaded.firstError.empty()) std::printf("first load error: %s\n",
                                                    loaded.firstError.c_str());
        double decoded = 0;
        for (const auto& s : loaded.samples) decoded += s.seconds();
        std::printf("decoded audio total: %.1f s\n", decoded);
        return 0;
    }

    if (mode == "--render" && argc >= 4) {
        const double lengthMs = chart.lengthMs + 2000.0;
        const size_t frames = static_cast<size_t>(lengthMs * 48.0);
        std::vector<float> mix(frames * 2, 0.0f);
        for (const bms::Note& n : chart.notes) {
            if (n.wav <= 0 || static_cast<size_t>(n.wav) >= loaded.samples.size()) continue;
            const wav::Sample& s = loaded.samples[static_cast<size_t>(n.wav)];
            if (s.frames <= 0) continue;
            const size_t start = static_cast<size_t>(n.timeMs * 48.0);
            for (int i = 0; i < s.frames; i++) {
                const size_t dst = start + static_cast<size_t>(i);
                if (dst >= frames) break;
                mix[dst * 2 + 0] += s.pcm[static_cast<size_t>(i) * 2 + 0] / 32768.0f * 0.45f;
                mix[dst * 2 + 1] += s.pcm[static_cast<size_t>(i) * 2 + 1] / 32768.0f * 0.45f;
            }
        }
        // Report an RMS envelope so silence or holes are obvious without ears.
        const size_t window = 48000;  // 1 s
        std::printf("RMS per second:\n");
        for (size_t w = 0; w * window < frames; w++) {
            double acc = 0;
            size_t count = 0;
            for (size_t i = w * window; i < std::min((w + 1) * window, frames); i++) {
                acc += mix[i * 2] * mix[i * 2] + mix[i * 2 + 1] * mix[i * 2 + 1];
                count += 2;
            }
            const double rms = count ? std::sqrt(acc / count) : 0.0;
            if (w % 5 == 0) std::printf("  %3zus  %.4f%s\n", w, rms, rms < 0.001 ? "  (silence)" : "");
        }
        FILE* f = std::fopen(argv[3], "wb");
        if (f) {
            const uint32_t dataBytes = static_cast<uint32_t>(frames * 4);
            std::fwrite("RIFF", 1, 4, f);
            uint32_t riffSize = 36 + dataBytes;
            std::fwrite(&riffSize, 4, 1, f);
            std::fwrite("WAVEfmt ", 1, 8, f);
            uint32_t fmtSize = 16;
            std::fwrite(&fmtSize, 4, 1, f);
            uint16_t pcm = 1, channels = 2;
            uint32_t rate = 48000;
            uint32_t byteRate = rate * 4;
            uint16_t blockAlign = 4, bits = 16;
            std::fwrite(&pcm, 2, 1, f);
            std::fwrite(&channels, 2, 1, f);
            std::fwrite(&rate, 4, 1, f);
            std::fwrite(&byteRate, 4, 1, f);
            std::fwrite(&blockAlign, 2, 1, f);
            std::fwrite(&bits, 2, 1, f);
            std::fwrite("data", 1, 4, f);
            std::fwrite(&dataBytes, 4, 1, f);
            for (size_t i = 0; i < frames * 2; i++) {
                float v = mix[i];
                if (v > 1.0f) v = 1.0f;
                if (v < -1.0f) v = -1.0f;
                const int16_t s = static_cast<int16_t>(v * 32767.0f);
                std::fwrite(&s, 2, 1, f);
            }
            std::fclose(f);
            std::printf("wrote %s\n", argv[3]);
        }
        return 0;
    }

    std::printf("unknown mode: %s\n", mode.c_str());
    return 2;
}
